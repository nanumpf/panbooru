import QtQuick
import Panbooru
import "../kit"

// Close-up: the interval chip opened. A short list of intervals and the video rule, in the
// app's popup surface. Changes apply at once and are remembered.
Rectangle {
    width: 760; height: 470
    color: "#000000"
    Art { anchors.fill: parent; hue: 0.74; seed: 52; light: 0.42; opacity: 0.9 }

    SlideshowBar {
        id: bar
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 20
        intervalOpen: true
        progress: 0.62
    }

    PopupSurface {
        id: pop
        width: 236
        height: col.implicitHeight + 16
        // Centered over the chip (bar x + 10 + 3 buttons * 34 + spacing + spacer).
        x: bar.x + 10 + 3 * 34 + 4 * 4 + 4 + 17 - width / 2 + 9
        anchors.bottom: bar.top; anchors.bottomMargin: 8
        Column {
            id: col
            x: 6; y: 8
            width: parent.width - 12
            spacing: 0
            Text {
                text: qsTr("Interval"); leftPadding: 10; bottomPadding: 4
                color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily
            }
            Repeater {
                model: ["3 s", "5 s", "10 s", "20 s", "1 min"]
                Rectangle {
                    required property string modelData
                    required property int index
                    width: col.width; height: 30; radius: Theme.radiusMenuItem
                    color: index === 1 ? Theme.popupActive : index === 2 ? Theme.popupHover : "transparent"
                    Text {
                        x: 10; anchors.verticalCenter: parent.verticalCenter
                        text: modelData; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
                    }
                    Icon {
                        visible: index === 1
                        anchors.right: parent.right; anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        name: "check"; size: 15; color: Theme.text
                    }
                }
            }
            Rectangle { width: col.width; height: 1; color: Theme.separator; opacity: 0.7; y: 0 }
            Item { width: 1; height: 6 }
            Item {
                width: col.width; height: 44
                Column {
                    x: 10; anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Text { text: qsTr("Play videos to end"); color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                    Text { text: qsTr("At most 2 min"); color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily }
                }
                PbSwitch {
                    anchors.right: parent.right; anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    checked: true
                }
            }
        }
    }
}
