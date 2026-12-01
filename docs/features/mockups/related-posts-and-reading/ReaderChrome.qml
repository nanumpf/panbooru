import QtQuick
import Panbooru

// Reading mode chrome: back button (top left), title + page pill (top center), and a small
// glass bar (top right) with the Scroll/Pages switch, fullscreen and the details toggle.
Item {
    id: root
    property string title: ""
    property int page: 1
    property int pages: 1
    property string mode: "scroll" // or "pages"
    property bool loadingMore: false
    anchors.fill: parent

    component Glass: Rectangle {
        color: "#8714171b"; border.width: 1; border.color: "#12ffffff"
    }

    Glass {
        x: 20; y: 20; width: 44; height: 44; radius: 22
        Icon { anchors.centerIn: parent; name: "left"; color: "white"; size: 20 }
    }

    Glass {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 24; height: 36; radius: 18
        width: titleRow.width + 32
        Row {
            id: titleRow
            anchors.centerIn: parent
            spacing: 12
            Text {
                text: root.title
                color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily
                anchors.verticalCenter: parent.verticalCenter
            }
            Rectangle { width: 1; height: 14; color: "#30ffffff"; anchors.verticalCenter: parent.verticalCenter }
            Text {
                text: root.page + " / " + root.pages
                color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
                font.features: { "tnum": 1 }
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    Glass {
        anchors.right: parent.right; anchors.rightMargin: 8
        y: 8; height: 48; radius: 14
        width: barRow.width + 10
        Row {
            id: barRow
            anchors.centerIn: parent
            spacing: 2
            // Segmented Scroll / Pages switch.
            Rectangle {
                width: seg.width + 6; height: 32; radius: 9
                color: "#14ffffff"
                anchors.verticalCenter: parent.verticalCenter
                Row {
                    id: seg
                    anchors.centerIn: parent
                    spacing: 0
                    Repeater {
                        model: [{ id: "scroll", label: qsTr("Scroll") }, { id: "pages", label: qsTr("Pages") }]
                        Rectangle {
                            required property var modelData
                            width: segText.implicitWidth + 22; height: 26; radius: 7
                            color: root.mode === modelData.id ? "#33ffffff" : "transparent"
                            Text {
                                id: segText
                                anchors.centerIn: parent
                                text: modelData.label
                                color: root.mode === modelData.id ? "white" : Theme.textMuted
                                font.pixelSize: 12; font.family: Theme.fontFamily
                            }
                        }
                    }
                }
            }
            Item { width: 6; height: 1 }
            Repeater {
                model: ["full", "panel"]
                Item {
                    required property string modelData
                    width: 38; height: 38
                    anchors.verticalCenter: parent.verticalCenter
                    Icon { anchors.centerIn: parent; name: modelData; color: "white"; size: 18 }
                }
            }
        }
    }
}
