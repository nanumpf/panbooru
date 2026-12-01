import QtQuick
import Panbooru

// Static copy of PbToolTip's look with rich content: rows of {s, c, size?} segments.
Rectangle {
    id: root
    property var segs: []
    property string shortcut: ""
    width: r.implicitWidth + 20; height: 28
    radius: 8
    color: "#f2181b21"
    border.width: 1
    border.color: Theme.popupBorder
    Row {
        id: r
        x: 10; anchors.verticalCenter: parent.verticalCenter
        spacing: 6
        Repeater {
            model: root.segs
            Text { required property var modelData; text: modelData.s; color: modelData.c
                   font.pixelSize: modelData.size || 12; font.family: Theme.fontFamily
                   anchors.verticalCenter: parent.verticalCenter }
        }
        KeyCaps { shortcut: root.shortcut; anchors.verticalCenter: parent.verticalCenter }
    }
}
