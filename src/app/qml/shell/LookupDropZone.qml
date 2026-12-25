import QtQuick
import QtQuick.Shapes
import Panbooru

// The page area as a target for an image dragged in from another app: one dashed zone, shown
// at once while something that can be looked up is over it (ImageDropArea decides).
ImageDropArea {
    id: zone
    objectName: "lookupDropZone"
    lookup: ImageLookup

    Rectangle {
        objectName: "lookupDropHint"
        anchors.fill: parent
        visible: zone.active
        color: Qt.alpha(Theme.background, 0.8)

        Shape {
            anchors.fill: parent
            anchors.margins: 17
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: Theme.blue
                strokeWidth: 2
                strokeStyle: ShapePath.DashLine
                dashPattern: [6, 5]
                fillColor: "transparent"
                PathRectangle {
                    width: Math.max(0, zone.width - 34)
                    height: Math.max(0, zone.height - 34)
                    radius: Theme.squircleRadius
                }
            }
        }

        Column {
            anchors.centerIn: parent
            spacing: 14
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                name: "search"
                size: 28
                color: Theme.blue
            }
            Text {
                textFormat: Text.PlainText
                text: qsTr("Find on Gelbooru")
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.Medium
                font.family: Theme.fontFamily
            }
        }
    }
}
