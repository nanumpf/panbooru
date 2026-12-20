import QtQuick
import Panbooru

// The arrow of a back / forward trackpad swipe: follows the fingers in from the page's edge and
// lights up once lifting them navigates. Fills the page; `direction` and `progress` are
// SwipeNavigation's.
Item {
    id: root

    property int direction: 0
    property real progress: 0
    readonly property bool armed: progress >= 1

    visible: direction !== 0
    clip: true

    Rectangle {
        readonly property real shown: -width + (width + 16) * root.progress
        width: 44
        height: 44
        radius: 22
        x: root.direction < 0 ? shown : root.width - width - shown
        anchors.verticalCenter: parent.verticalCenter
        color: root.armed ? Theme.primaryBg : Theme.popupBg
        border.width: 1
        border.color: root.armed ? Theme.primaryBg : Theme.popupBorder
        Icon {
            anchors.centerIn: parent
            name: root.direction < 0 ? "left" : "right"
            size: 22
            color: root.armed ? Theme.primaryText : Theme.textMuted
        }
    }
}
