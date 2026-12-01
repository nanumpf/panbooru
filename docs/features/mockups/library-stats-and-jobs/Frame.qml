import QtQuick
import Panbooru

// AppFrame variant built on the local SideBar (which has a task-strip footer slot).
Rectangle {
    id: root
    width: 1440
    height: 900
    color: Theme.background
    property alias sidebar: side
    default property alias content: area.data
    SideBar { id: side; height: parent.height }
    Item {
        id: area
        x: side.width
        width: parent.width - x
        height: parent.height
        clip: true
    }
}
