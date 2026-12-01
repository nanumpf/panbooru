import QtQuick
import Panbooru

// Bottom-left viewer chip shown only while a lower tier than the preference is on screen.
// Text: the tier ("Sample"); a 14 px ring fills while the better file arrives. Hovered, it
// widens to offer "Load original" (or "Loading original" with the percentage once forced).
Rectangle {
    id: root
    property string tier: qsTr("Sample")
    property real progress: 0.35
    property bool hovered: false
    property bool loading: true
    color: "#b3101318"
    border.width: 1
    border.color: "#1affffff"
    radius: 15
    height: 30
    width: row.width + 20

    Row {
        id: row
        x: 10; anchors.verticalCenter: parent.verticalCenter
        spacing: 8
        // Progress ring (track + arc drawn with Canvas).
        Canvas {
            visible: root.loading
            width: 14; height: 14
            anchors.verticalCenter: parent.verticalCenter
            onPaint: {
                const c = getContext("2d");
                c.reset();
                c.lineWidth = 2;
                c.strokeStyle = "rgba(255,255,255,0.18)";
                c.beginPath(); c.arc(7, 7, 5.5, 0, Math.PI * 2); c.stroke();
                c.strokeStyle = "rgba(255,255,255,0.85)";
                c.lineCap = "round";
                c.beginPath(); c.arc(7, 7, 5.5, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * root.progress); c.stroke();
            }
        }
        Text {
            text: root.tier
            color: root.hovered ? Theme.text : Theme.textMuted
            font.pixelSize: 12; font.family: Theme.fontFamily
            anchors.verticalCenter: parent.verticalCenter
        }
        Rectangle {
            visible: root.hovered
            width: 1; height: 14; color: "#30ffffff"
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            visible: root.hovered
            text: qsTr("Load original")
            color: "white"; font.pixelSize: 12; font.family: Theme.fontFamily
            font.underline: true
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
