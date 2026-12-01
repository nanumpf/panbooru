import QtQuick
import Panbooru

// Four minimal ways to show which view came from which, as sidebar crops.
Rectangle {
    id: page
    width: 1440
    height: 640
    color: Theme.background

    readonly property color red: Theme.red
    readonly property color green: Theme.green
    readonly property color pink: Theme.pink
    readonly property color blue: Theme.blue

    component Caption: Column {
        property string head
        property string body
        spacing: 6
        width: 246
        Text { text: parent.head; color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        Text { text: parent.body; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
               width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.15 }
    }
    component Frame: Rectangle {
        color: "transparent"; radius: 12
        border.width: 1; border.color: "#232730"
    }

    Row {
        x: 64; y: 40
        spacing: 92

        // A: indent at rest, hairlines only while a family member is hovered.
        Column {
            spacing: 18
            Caption { head: "A  Indent, lines on hover"; body: "Children sit under their parent, 16 px in. Hairlines appear only while a row of the family is hovered." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky" },
                        { label: "kantoku", icon: "artist", tint: page.red, active: true, lines: true, stem: true },
                        { label: "hatsune miku", icon: "character", tint: page.green, depth: 1, lines: true, hovered: true, stem: true },
                        { label: "vocaloid", tint: page.pink, depth: 2, lines: true, last: true, pass: [0] },
                        { label: "school uniform", depth: 1, lines: true, last: true },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: page.red },
                        { label: "night city", depth: 1 },
                        { label: "ponytail" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }

        // B: a faint guide line that is always there.
        Column {
            spacing: 18
            Caption { head: "B  Quiet guide"; body: "A 1 px guide in the icon column, always visible but barely there. No elbows, no hover state." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    lineColor: "#2a2e37"
                    rows: [
                        { label: "scenery sky" },
                        { label: "kantoku", icon: "artist", tint: page.red, active: true, lines: true, stem: true },
                        { label: "hatsune miku", icon: "character", tint: page.green, depth: 1, lines: true, elbow: false, pass: [0], stem: true },
                        { label: "vocaloid", tint: page.pink, depth: 2, lines: true, elbow: false, pass: [0], half: [1] },
                        { label: "school uniform", depth: 1, lines: true, elbow: false, half: [0] },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: page.red, lines: true, stem: true },
                        { label: "night city", depth: 1, lines: true, elbow: false, half: [0] },
                        { label: "ponytail" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }

        // C: families as collapsible groups.
        Column {
            spacing: 18
            Caption { head: "C  Collapsible families"; body: "A root with children gets a chevron and a count when folded. Clear for big trees, but adds controls." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky" },
                        { label: "kantoku", icon: "artist", tint: page.red, active: true, chevron: "down" },
                        { label: "hatsune miku", icon: "character", tint: page.green, depth: 1 },
                        { label: "vocaloid", tint: page.pink, depth: 2 },
                        { label: "school uniform", depth: 1 },
                        { label: "1girl solo", chevron: "right", trailing: "4" },
                        { label: "wlop", icon: "artist", tint: page.red, chevron: "right", trailing: "1" },
                        { label: "ponytail" },
                        { label: "long hair" }
                    ]
                }
                Frame { anchors.fill: parent }
            }
        }

        // D: flat list, the lineage only in a hover breadcrumb.
        Column {
            spacing: 18
            Caption { head: "D  Breadcrumb on hover"; body: "Nothing changes in the list. Hovering a view shows where it came from in its tooltip." }
            Item {
                width: 248; height: 470
                SidebarCrop {
                    id: dCrop
                    x: 1; y: 1; height: 468
                    rows: [
                        { label: "scenery sky" },
                        { label: "kantoku", icon: "artist", tint: page.red, active: true },
                        { label: "hatsune miku", icon: "character", tint: page.green },
                        { label: "vocaloid", tint: page.pink, hovered: true },
                        { label: "school uniform" },
                        { label: "1girl solo" },
                        { label: "wlop", icon: "artist", tint: page.red },
                        { label: "night city" },
                        { label: "ponytail" }
                    ]
                    TipMock {
                        x: 40; y: dCrop.listY + 4 * 35 + 2
                        rich: "<font color='#8f99aa'>From</font> <font color='#eb8492'>kantoku</font> <font color='#8f99aa'>›</font> <font color='#99c8a3'>hatsune miku</font>"
                    }
                }
                Frame { anchors.fill: parent }
            }
        }
    }
}
