import QtQuick
import QtQuick.Shapes
import Panbooru

// Compact review readout ("165 left of 477", or "312 reviewed" while the total is unknown) with a
// progress ring and an optional Continue button. `progress` is Workspace.progressFor(viewId):
// {furthest, total, known, percent, count, totalText, left, leftText, title}. Used by the
// gallery's floating pill while an album is armed.
Item {
    id: root

    property var progress: ({})
    property bool showContinue: false
    signal continueClicked(Item button)

    readonly property bool valid: progress && progress.furthest > 0
    implicitWidth: row.implicitWidth
    implicitHeight: 26

    Row {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8

        Shape {
            visible: root.valid && root.progress.known
            width: 16; height: 16
            anchors.verticalCenter: parent.verticalCenter
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: "#1fffffff"
                strokeWidth: 2.5
                fillColor: "transparent"
                PathAngleArc { centerX: 8; centerY: 8; radiusX: 6; radiusY: 6; startAngle: 0; sweepAngle: 360 }
            }
            ShapePath {
                strokeColor: Theme.blue
                strokeWidth: 2.5
                capStyle: ShapePath.RoundCap
                fillColor: "transparent"
                PathAngleArc {
                    centerX: 8; centerY: 8; radiusX: 6; radiusY: 6
                    startAngle: -90
                    sweepAngle: 360 * Math.max(3, root.valid ? root.progress.percent : 0) / 100
                }
            }
        }

        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            Text {
                textFormat: Text.PlainText
                text: !root.valid ? "" : root.progress.known ? root.progress.leftText : root.progress.count
                color: "#eef0f5"
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                text: !root.valid ? "" : root.progress.known ? qsTr("left of %1").arg(root.progress.totalText)
                                                             : qsTr("reviewed")
                color: "#9aa1b0"
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
        }

        Rectangle {
            id: continueButton
            visible: root.showContinue
            anchors.verticalCenter: parent.verticalCenter
            height: 26
            width: continueText.implicitWidth + 22
            radius: 13
            color: continueArea.containsMouse ? "#428fb5e5" : "#298fb5e5"
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.onPressAction: root.continueClicked(continueButton)
            Accessible.name: qsTr("Continue")
            Text {
                id: continueText
                anchors.centerIn: parent
                text: qsTr("Continue")
                color: Theme.blue
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                font.family: Theme.fontFamily
            }
            MouseArea {
                id: continueArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.continueClicked(continueButton)
            }
            Keys.onReturnPressed: root.continueClicked(continueButton)
            Keys.onSpacePressed: root.continueClicked(continueButton)
            FocusRing { baseRadius: 13; shown: continueButton.activeFocus }
        }
    }

    HoverHandler { id: hover }
    PbToolTip {
        visible: hover.hovered && root.valid
        text: root.valid ? root.progress.title : ""
    }
}
