import QtQuick
import QtQuick.Layouts
import Panbooru

// Import sheet's left column: where to import from.
Column {
    id: root
    property int current: 0
    width: 196
    spacing: 2
    Repeater {
        model: [ { t: "Panbooru", s: "Link, .panbooru file or package" },
                 { t: "Hydrus", s: "Running client, Client API" },
                 { t: "Eagle", s: "A .library folder" },
                 { t: "Folder", s: "gallery-dl, Grabber, sidecars" } ]
        Rectangle {
            required property var modelData
            required property int index
            width: root.width; height: 50
            radius: Theme.radiusMenuItem + 2
            color: index === root.current ? Theme.popupActive : "transparent"
            Column {
                x: 12; anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text { text: modelData.t; color: Theme.text; font.pixelSize: Theme.fontSize
                       font.weight: index === root.current ? Font.Medium : Font.Normal; font.family: Theme.fontFamily }
                Text { text: modelData.s; color: index === root.current ? Theme.textMuted : Theme.textFaint
                       font.pixelSize: 11; font.family: Theme.fontFamily }
            }
        }
    }
}
