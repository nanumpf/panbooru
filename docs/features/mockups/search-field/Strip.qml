import QtQuick
import Panbooru

// One labelled row of a close-up sheet: a short title and note on the left, the content right.
Item {
    id: root
    property string title
    property string note
    property real labelWidth: 210
    property bool labelTop: false
    default property alias content: slot.data
    width: parent ? parent.width : 1200
    height: 74
    Column {
        width: root.labelWidth - 20
        y: root.labelTop ? 18 : (root.height - height) / 2 - 6
        spacing: 3
        Text { text: root.title; color: Theme.text; font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        Text { text: root.note; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
               width: parent.width; wrapMode: Text.WordWrap; visible: text !== "" }
    }
    Item { id: slot; x: root.labelWidth; width: root.width - root.labelWidth; height: root.height }
}
