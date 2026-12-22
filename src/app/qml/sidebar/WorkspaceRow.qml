import QtQuick
import QtQuick.Layouts
import Panbooru

// One workspace in the workspace picker: safe-mode shield, name, "Last used" line, and Open /
// Rename / Delete. The 30 px buttons sit as far from the right as from the top and bottom
// ((56 - 30) / 2 = 13); the name block starts the same distance from the left. In the phone layout
// the buttons are touch size, on their own line under the name.
Rectangle {
    id: root

    property string name
    property string detail
    property bool safe: false
    property bool busy: false

    signal openRequested()
    signal renameRequested()
    signal deleteRequested()

    readonly property real inset: 13
    readonly property real buttonHeight: Math.max(30, Theme.touchTarget)

    height: Shell.compact ? inset + rowText.height + 6 + buttonHeight + 6 : 56
    radius: 10
    color: "#08ffffff"

    ColumnLayout {
        id: rowText
        objectName: "rowText"
        x: root.inset
        y: Shell.compact ? root.inset : Theme.centred(root.height, height)
        width: (Shell.compact ? root.width - root.inset : buttons.x - 6) - x
        spacing: 2
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            // Safe workspace: an indicator, not a control.
            Icon {
                visible: root.safe
                name: "rating"
                size: 14
                color: Theme.green
                Accessible.ignored: false
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Safe workspace")
                HoverHandler { id: shieldHover }
                PbToolTip { visible: shieldHover.hovered; text: qsTr("Safe workspace") }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.name
                color: Theme.text
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }
        Text {
            textFormat: Text.PlainText
            text: root.detail
            color: Theme.textMuted
            font.pixelSize: 11
        }
    }

    RowLayout {
        id: buttons
        objectName: "rowButtons"
        anchors.right: parent.right
        anchors.rightMargin: Shell.compact ? 6 : root.inset
        y: Shell.compact ? root.height - height - 6 : Theme.centred(root.height, height)
        height: root.buttonHeight
        spacing: 6
        PbButton {
            text: qsTr("Open")
            variant: "primary"
            enabled: !root.busy
            implicitHeight: root.buttonHeight
            onClicked: root.openRequested()
        }
        PbButton {
            text: qsTr("Rename")
            variant: "quiet"
            implicitHeight: root.buttonHeight
            onClicked: root.renameRequested()
        }
        PbButton {
            text: qsTr("Delete")
            variant: "quiet"
            implicitHeight: root.buttonHeight
            onClicked: root.deleteRequested()
        }
    }
}
