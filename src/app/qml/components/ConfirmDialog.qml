import QtQuick
import Panbooru

// "Delete this album?" style confirmation. With danger: true the confirm button is red and
// initial focus is on Cancel, so a stray Enter cannot confirm.
//   ConfirmDialog { title: "Delete this album?"; confirmText: "Delete album"; danger: true
//       onAccepted: ... }
PbDialog {
    id: root

    property string message

    Text {
        textFormat: Text.PlainText
        width: parent.width
        visible: root.message.length > 0
        text: root.message
        color: "#929daf"
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
        wrapMode: Text.Wrap
    }
}
