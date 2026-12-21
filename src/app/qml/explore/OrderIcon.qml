import QtQuick
import Panbooru

// The current order's icon in the search bar.
Item {
    id: root

    property string iconName
    property int size: 17
    property color color: Theme.text

    implicitWidth: size
    implicitHeight: size

    Icon {
        name: root.iconName
        size: root.size
        color: root.color
    }
}
