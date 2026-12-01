import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Viewer, right after W / the heart: a one-line glass hint under the icon bar suggests the
// closest album. It fades after 6 s, on navigation, or on Esc; it never adds by itself.
ViewerFrame {
    id: frame
    hue: 0.58; seed: 31; aspect: 0.75
    favorite: true
    Rectangle {
        anchors.right: parent.right; anchors.rightMargin: 8
        y: 8 + 48 + 8
        width: hint.implicitWidth + 24; height: 44; radius: 14
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        RowLayout {
            id: hint
            anchors.verticalCenter: parent.verticalCenter
            x: 14
            spacing: 10
            Tile { width: 22; height: 22; radius: 6; hue: 0.58; seed: 7 }
            Text { text: qsTr("Add to <b>Wallpapers</b>?"); textFormat: Text.StyledText; color: "white"
                   font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            Rectangle {
                width: addT.implicitWidth + 22; height: 26; radius: 13
                color: "#298fb5e5"
                Text { id: addT; anchors.centerIn: parent; text: qsTr("Add"); color: Theme.blue
                       font.pixelSize: Theme.fontSize; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
            }
            Icon { name: "x"; size: 14; color: "#9aa1b0" }
        }
    }
}
