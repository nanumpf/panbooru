import QtQuick
import Panbooru
import "../kit"

// Reading mode, vertical scroll: pages stacked edge to edge at a fixed column width, scrolled
// continuously. Page 4 of 12 fills most of the view; page 5 below is still loading (a sized
// placeholder, so nothing jumps). A hairline rail on the right shows position and loaded range.
Rectangle {
    width: 1440; height: 900
    color: Theme.background

    readonly property real colW: 680
    readonly property real gap: 6

    Item {
        id: pageColumn
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.colW; height: parent.height
        clip: true
        Column {
            y: -600
            spacing: 6
            Repeater {
                model: [
                    { h: 700, hue: 0.08, seed: 3 },
                    { h: 700, hue: 0.07, seed: 4 },
                    { h: 700, hue: 0.09, seed: 5, loading: true }
                ]
                Item {
                    required property var modelData
                    width: pageColumn.width; height: modelData.h
                    Art {
                        visible: !modelData.loading
                        anchors.fill: parent
                        hue: modelData.hue; seed: modelData.seed; light: 0.55; sat: 0.35
                    }
                    Rectangle {
                        visible: !!modelData.loading
                        anchors.fill: parent
                        color: Theme.tileBg
                        Spinner { anchors.horizontalCenter: parent.horizontalCenter; y: 32; size: 22; color: Theme.textMuted }
                    }
                }
            }
        }
    }

    // Position rail: track, loaded range, current window.
    Item {
        anchors.right: parent.right; anchors.rightMargin: 14
        y: 120; width: 3; height: parent.height - 240
        Rectangle { anchors.fill: parent; radius: 1.5; color: "#1affffff" }
        Rectangle { width: parent.width; radius: 1.5; y: 0; height: parent.height * 6 / 12; color: "#33ffffff" }
        Rectangle { width: parent.width; radius: 1.5; y: parent.height * 3 / 12; height: parent.height / 12; color: "white" }
    }

    ReaderChrome {
        title: "Rainy day short comic"
        page: 4; pages: 12
        mode: "scroll"
    }
}
