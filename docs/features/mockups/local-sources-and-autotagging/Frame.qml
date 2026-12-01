import QtQuick
import Panbooru
import "../kit"

// Copy of kit/AppFrame.qml using SidebarMock (task bar slot).
// A 1440x900 Panbooru window: sidebar on the left, `content` filling the rest.
//   AppFrame { sidebar.page: "favorites"; Gallery { ... } }
Rectangle {
    id: root
    width: 1440
    height: 900
    color: Theme.background
    property alias sidebar: side
    property bool showSidebar: true
    default property alias content: area.data
    readonly property alias contentArea: area
    SidebarMock { id: side; visible: root.showSidebar; height: parent.height }
    Item {
        id: area
        x: root.showSidebar ? side.width : 0
        width: parent.width - x
        height: parent.height
        clip: true
    }
}
