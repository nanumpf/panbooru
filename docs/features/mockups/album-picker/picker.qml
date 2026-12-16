import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Album picker. Left: just opened on a post in two albums, Wallpapers is the quick add album and
// the pointer is on Night scenes. Right: typing a name no album has.
Rectangle {
    width: 620
    height: 330
    color: "#12151b"

    component Field: Rectangle {
        property string text
        property bool placeholder
        Layout.fillWidth: true
        implicitHeight: 28
        radius: Theme.radiusField; color: Theme.fieldBg; border.width: 1; border.color: Theme.focus
        Icon { x: 6; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 16; color: Theme.textMuted }
        Text { x: 30; anchors.verticalCenter: parent.verticalCenter; text: parent.text
               color: parent.placeholder ? Theme.textFaint : Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
    }

    component Row2: Item {
        id: r
        property string name
        property real hue
        property int seed
        property bool hot
        property bool armed
        property bool create
        Layout.fillWidth: true
        implicitHeight: 28
        Rectangle { anchors.fill: parent; radius: Theme.radiusMenuItem; color: r.hot ? Theme.popupHover : "transparent" }
        SquircleMask { visible: !r.create; x: 4; anchors.verticalCenter: parent.verticalCenter; width: 20; height: 20; radius: 6
                       Art { anchors.fill: parent; hue: r.hue; seed: r.seed } }
        Icon { visible: r.create; x: 6; anchors.verticalCenter: parent.verticalCenter; name: "plus"; size: 16; color: Theme.text }
        Text { x: 32; anchors.verticalCenter: parent.verticalCenter; text: r.name; color: Theme.text
               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        Icon { visible: !r.create && (r.armed || r.hot); x: parent.width - 2 - 19; anchors.verticalCenter: parent.verticalCenter
               name: "target"; size: 14; color: r.armed ? Theme.green : Theme.textMuted }
    }

    component Line: Item {
        Layout.fillWidth: true; implicitHeight: 9
        Rectangle { x: 8; width: parent.width - 16; height: 1; anchors.verticalCenter: parent.verticalCenter; color: Theme.separator }
    }

    PopupSurface {
        x: 24; y: 24; width: 252; height: a.implicitHeight + 12
        ColumnLayout {
            id: a
            x: 6; y: 6; width: 240; spacing: 4
            Field { text: "Find or create album"; placeholder: true }
            ColumnLayout {
                spacing: 0; Layout.fillWidth: true
                Row2 { name: "Wallpapers"; hue: 0.55; seed: 11; armed: true }
                Row2 { name: "Kantoku best"; hue: 0.95; seed: 3 }
                Line {}
                Row2 { name: "Night scenes"; hue: 0.62; seed: 8; hot: true }
                Row2 { name: "Sketches"; hue: 0.12; seed: 5 }
                Row2 { name: "To sort"; hue: 0.4; seed: 2 }
            }
        }
    }

    PopupSurface {
        x: 320; y: 24; width: 252; height: b.implicitHeight + 12
        ColumnLayout {
            id: b
            x: 6; y: 6; width: 240; spacing: 4
            Field { text: "Ske" }
            ColumnLayout {
                spacing: 0; Layout.fillWidth: true
                Row2 { name: "Sketches"; hue: 0.12; seed: 5; hot: true }
                Row2 { name: "Create album “Ske”"; create: true }
            }
        }
    }
}
