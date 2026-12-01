import QtQuick
import Panbooru
import "../kit"

// Reading mode, page turn: one page fitted to the window, the viewer's edge buttons, and a
// segmented page bar at the bottom (one segment per page; ready pages lighter, current white).
Rectangle {
    width: 1440; height: 900
    color: Theme.background

    Art {
        id: pageArt
        readonly property real h: parent.height - 16 - 84
        height: h; width: h * 0.7
        anchors.horizontalCenter: parent.horizontalCenter
        y: 16
        hue: 0.07; seed: 4; light: 0.55; sat: 0.35
    }

    component EdgeButton: Rectangle {
        property string iconName
        width: 44; height: 44; radius: 22
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        Icon { anchors.centerIn: parent; name: parent.iconName; color: "white"; size: 20 }
    }
    EdgeButton { x: 22; y: parent.height / 2 - 22; iconName: "left" }
    EdgeButton { x: parent.width - 66; y: parent.height / 2 - 22; iconName: "right" }

    // Segmented page bar.
    Rectangle {
        id: bar
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 18
        width: segs.width + 28; height: 30; radius: 15
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        Row {
            id: segs
            anchors.centerIn: parent
            spacing: 4
            Repeater {
                model: 12
                Rectangle {
                    required property int index
                    width: 26; height: 4; radius: 2
                    color: index === 3 ? "white" : index < 7 ? "#66ffffff" : "#22ffffff"
                }
            }
        }
    }
    // Hover label above a segment (shown for segment 9, not yet loaded).
    Rectangle {
        x: bar.x + 14 + 8 * 30 + 13 - width / 2
        anchors.bottom: bar.top; anchors.bottomMargin: 8
        width: hoverText.implicitWidth + 16; height: 24; radius: 7
        color: Theme.popupBg; border.width: 1; border.color: Theme.popupBorder
        Text { id: hoverText; anchors.centerIn: parent; text: qsTr("Page 9"); color: Theme.text; font.pixelSize: 11; font.family: Theme.fontFamily }
    }

    ReaderChrome {
        title: "Rainy day short comic"
        page: 4; pages: 12
        mode: "pages"
    }
}
