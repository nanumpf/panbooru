import QtQuick
import QtQuick.Layouts
import Panbooru

// Static copy of components/ContextMenu.qml's look (PopupSurface, 32 px items, key caps,
// separators). items: [{label, icon, shortcut, danger, disabled, separator, hot, detail, submenu}]
PopupSurface {
    id: root
    property var items: []
    property real minWidth: 190
    width: col.implicitWidth + 12
    height: col.implicitHeight + 12
    ColumnLayout {
        id: col
        x: 6; y: 6
        spacing: 0
        Repeater {
            model: root.items
            ColumnLayout {
                id: row
                required property var modelData
                required property int index
                Layout.fillWidth: true
                spacing: 0
                Rectangle {
                    visible: row.modelData.separator === true && row.index > 0
                    Layout.fillWidth: true
                    Layout.topMargin: 5; Layout.bottomMargin: 5; Layout.leftMargin: 4; Layout.rightMargin: 4
                    implicitHeight: 1
                    color: Theme.separator
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitWidth: Math.max(root.minWidth, label.implicitWidth + 26 + caps.width
                                            + (detail.visible ? detail.implicitWidth + 12 : 0)
                                            + (sub.visible ? 22 : 0) + 36)
                    implicitHeight: 32
                    radius: Theme.radiusMenuItem
                    color: row.modelData.hot ? Theme.popupHover : "transparent"
                    opacity: row.modelData.disabled ? 0.38 : 1
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10; anchors.rightMargin: 10
                        spacing: 10
                        Icon {
                            visible: root.items.some(it => !!it.icon)
                            name: row.modelData.icon || ""
                            size: 16
                            color: row.modelData.danger ? Theme.danger : Theme.text
                            Layout.preferredWidth: 16; Layout.preferredHeight: 16
                        }
                        Text {
                            id: label
                            Layout.fillWidth: true
                            text: row.modelData.label
                            color: row.modelData.danger ? Theme.danger : Theme.text
                            font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
                        }
                        Text {
                            id: detail
                            visible: !!row.modelData.detail
                            text: row.modelData.detail || ""
                            color: Theme.textFaint
                            font.pixelSize: 12; font.family: Theme.fontFamily
                        }
                        KeyCaps { id: caps; shortcut: row.modelData.shortcut || "" }
                        Icon {
                            id: sub
                            visible: !!row.modelData.submenu
                            name: "right"; size: 14; color: Theme.textMuted
                            Layout.preferredWidth: 14; Layout.preferredHeight: 14
                        }
                    }
                }
            }
        }
    }
}
