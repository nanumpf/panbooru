import QtQuick
import QtQuick.Layouts
import Panbooru

// Centered placeholder: optional icon, one title, optional dim line, and a slot for an action.
//   EmptyState { iconName: "heart"; title: "No favorites yet"; PbButton { text: "Browse" } }
Item {
    id: root

    default property alias actions: actionRow.data
    property string iconName
    property string title
    property string description

    implicitWidth: 360
    implicitHeight: column.implicitHeight

    ColumnLayout {
        id: column
        anchors.centerIn: parent
        width: Math.min(parent.width, 360)
        spacing: 12

        Icon {
            visible: root.iconName.length > 0
            name: root.iconName
            size: 32
            color: Theme.textFaint
            Layout.alignment: Qt.AlignHCenter
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: root.title
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.Medium
            font.family: Theme.fontFamily
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
        Text {
            textFormat: Text.PlainText
            visible: root.description.length > 0
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: root.description
            color: Theme.textFaint
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
            wrapMode: Text.Wrap
        }
        Row {
            id: actionRow
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 4
            spacing: 8
        }
    }
}
