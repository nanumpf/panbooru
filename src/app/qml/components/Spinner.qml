import QtQuick
import QtQuick.Shapes
import Panbooru

// Indeterminate activity ring.
Item {
    id: root
    property int size: 20
    property color color: Theme.accent
    property real thickness: 2.5
    property bool running: true

    implicitWidth: size
    implicitHeight: size
    visible: running
    Accessible.role: Accessible.ProgressBar
    Accessible.name: qsTr("Loading")

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        layer.enabled: false

        ShapePath {
            strokeColor: Qt.alpha(root.color, 0.18)
            strokeWidth: root.thickness
            fillColor: "transparent"
            PathAngleArc {
                centerX: root.size / 2; centerY: root.size / 2
                radiusX: root.size / 2 - root.thickness / 2; radiusY: radiusX
                startAngle: 0; sweepAngle: 360
            }
        }
        ShapePath {
            strokeColor: root.color
            strokeWidth: root.thickness
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathAngleArc {
                centerX: root.size / 2; centerY: root.size / 2
                radiusX: root.size / 2 - root.thickness / 2; radiusY: radiusX
                startAngle: -90; sweepAngle: 100
            }
        }
        RotationAnimator on rotation {
            from: 0; to: 360
            duration: 900
            loops: Animation.Infinite
            running: root.running && root.visible
        }
    }
}
