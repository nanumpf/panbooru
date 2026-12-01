import QtQuick
import Panbooru

// What closing does to lineage: closing a parent promotes its children in place; Close branch
// removes the whole family and offers one undo.
Rectangle {
    id: page
    width: 1440; height: 640
    color: Theme.background

    component Caption: Column {
        property string head
        property string body
        spacing: 6
        width: 246
        height: 70
        Text { text: parent.head; color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        Text { text: parent.body; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
               width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.15 }
    }
    component Frame: Rectangle { color: "transparent"; radius: 12; border.width: 1; border.color: "#232730" }
    component Arrow: Item {
        width: 60; height: 470
        Icon { anchors.centerIn: parent; anchors.verticalCenterOffset: -40; name: "right"; size: 22; color: Theme.textFaint }
    }

    Row {
        x: 64; y: 40
        spacing: 92
        Column {
            spacing: 18
            Caption { head: "Before"; body: "kantoku has two children; hatsune miku has one of its own." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky" },
                        { label: "kantoku", icon: "artist", tint: Theme.red, active: true, hovered: true },
                        { label: "hatsune miku", icon: "character", tint: Theme.green, depth: 1 },
                        { label: "vocaloid", tint: Theme.pink, depth: 2 },
                        { label: "school uniform", depth: 1 },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: Theme.red },
                        { label: "night city", depth: 1 },
                        { label: "ponytail" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }
        Column {
            spacing: 18
            Caption { head: "Close view (kantoku)"; body: "Children move up one level and keep their place. Nothing else moves." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky" },
                        { label: "hatsune miku", icon: "character", tint: Theme.green, active: true },
                        { label: "vocaloid", tint: Theme.pink, depth: 1 },
                        { label: "school uniform" },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: Theme.red },
                        { label: "night city", depth: 1 },
                        { label: "ponytail" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }
        Column {
            spacing: 18
            Caption { head: "Close branch (kantoku)"; body: "The view and everything opened from it go. One toast, one undo; Shift+T restores them too." }
            Item {
                id: branchBox
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky", active: true },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: Theme.red },
                        { label: "night city", depth: 1 },
                        { label: "ponytail" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }
        Column {
            spacing: 18
            Caption { head: "Toast after a bulk close"; body: "Bottom center of the window, like other toasts. Undo reopens all of them in place." }
            Item {
                width: 248; height: 470
                PopupSurface {
                    y: 40
                    radius: height / 2
                    color: Theme.toastInfoBg; border.color: Theme.toastInfoBorder
                    shadowStrength: 0.5
                    height: 36; width: toastRow.implicitWidth + 18
                    Row {
                        id: toastRow
                        anchors.verticalCenter: parent.verticalCenter
                        x: 12; spacing: 8
                        Icon { name: "check"; size: 16; color: Theme.toastInfoAccent; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: "Closed 4 views"; color: "#e8ecf4"; font.pixelSize: 13; font.family: Theme.fontFamily
                               anchors.verticalCenter: parent.verticalCenter }
                        Rectangle {
                            width: undoText.implicitWidth + 22; height: 26; radius: 13
                            color: Qt.alpha(Theme.toastInfoAccent, 0.16)
                            anchors.verticalCenter: parent.verticalCenter
                            Text { id: undoText; anchors.centerIn: parent; text: "Undo"; color: Theme.toastInfoAccent
                                   font.pixelSize: 13; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
                        }
                    }
                }
            }
        }
    }
}
