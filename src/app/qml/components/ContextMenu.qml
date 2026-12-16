import QtQuick
import QtQuick.Layouts
import Panbooru

// Shared custom context menu (UI Decisions section 12). Opens at the cursor, below/right, flipping
// per axis and clamped to the window. Escape or an outside press closes it; Escape returns focus.
//
//   ContextMenu { id: menu; onTriggered: id => ... }
//   MouseArea { acceptedButtons: Qt.RightButton
//       onClicked: m => menu.show(this, m.x, m.y, [ {id: "open", label: "Open", icon: "external"},
//           {id: "del", label: "Delete", icon: "trash", danger: true, separator: true} ]) }
//
// Item fields: id, label, icon, shortcut ("Mod+Z"), danger, disabled, separator (rule above it),
// checked (true/false makes the item checkable: a trailing check mark when true).
Popover {
    id: root

    property var items: []
    property int currentIndex: -1
    signal triggered(string id)
    property var _callback: null

    surface.radius: Theme.radiusPopup

    /** Open at (x, y) in `item`'s coordinates; `callback(id)` is optional. */
    function show(item, x, y, menuItems, callback) {
        if (menuItems !== undefined)
            items = menuItems;
        _callback = callback || null;
        opener = item;
        currentIndex = -1;
        openAt(item, x, y);
    }

    function _step(dir) {
        const n = items.length;
        if (n === 0)
            return;
        let i = currentIndex;
        for (let k = 0; k < n; ++k) {
            i = i < 0 ? (dir > 0 ? 0 : n - 1) : (i + dir + n) % n;
            if (!items[i].disabled) {
                currentIndex = i;
                return;
            }
        }
    }

    function activate(index) {
        const it = items[index];
        if (!it || it.disabled)
            return;
        const cb = _callback;
        closeExplicit();
        root.triggered(it.id);
        if (cb)
            cb(it.id);
    }

    ColumnLayout {
        id: column
        spacing: 0
        focus: true

        Keys.onPressed: event => {
            switch (event.key) {
            case Qt.Key_Down: root._step(1); break;
            case Qt.Key_Up: root._step(-1); break;
            case Qt.Key_Home: root.currentIndex = -1; root._step(1); break;
            case Qt.Key_End: root.currentIndex = -1; root._step(-1); break;
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space: root.activate(root.currentIndex); break;
            default: return;
            }
            event.accepted = true;
        }

        Repeater {
            model: root.items
            delegate: ColumnLayout {
                id: row
                required property var modelData
                required property int index
                Layout.fillWidth: true
                spacing: 0

                Rectangle {
                    visible: row.modelData.separator === true && row.index > 0
                    Layout.fillWidth: true
                    Layout.topMargin: 5
                    Layout.bottomMargin: 5
                    Layout.leftMargin: 4
                    Layout.rightMargin: 4
                    implicitHeight: 1
                    color: Theme.separator
                }

                Rectangle {
                    id: entry
                    objectName: "menuEntry"
                    Layout.fillWidth: true
                    // With icons, the icon is centred in a square as tall as the item (8 from
                    // the left, top and bottom at 32 px) and the label starts at menuTextX.
                    readonly property real iconInset: (height - Theme.menuIconSize) / 2
                    readonly property real labelX: iconSlot.visible
                        ? Math.max(Theme.menuTextX, iconInset + Theme.menuIconSize + 10) : 10
                    implicitWidth: Math.max(190, labelX + label.implicitWidth
                                            + (caps.visible ? caps.width + 10 : 0)
                                            + (checkMark.visible ? 26 : 0) + 10)
                    implicitHeight: Math.max(Theme.menuRowHeight, Theme.touchTarget)
                    radius: Theme.radiusMenuItem
                    readonly property bool selected: root.currentIndex === row.index
                    readonly property bool off: row.modelData.disabled === true
                    color: selected && !off ? Theme.popupHover : "transparent"
                    opacity: off ? 0.38 : 1

                    Accessible.role: Accessible.MenuItem
                    Accessible.name: row.modelData.label
                    Accessible.checkable: row.modelData.checked !== undefined
                    Accessible.checked: row.modelData.checked === true

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: iconSlot.visible ? entry.iconInset : entry.labelX
                        anchors.rightMargin: 10
                        spacing: 10
                        Icon {
                            id: iconSlot
                            objectName: "menuIcon"
                            visible: root.items.some(it => !!it.icon)
                            name: row.modelData.icon || ""
                            size: Theme.menuIconSize
                            color: row.modelData.danger ? Theme.danger : Theme.text
                            Layout.preferredWidth: Theme.menuIconSize
                            Layout.preferredHeight: Theme.menuIconSize
                            Layout.rightMargin: entry.labelX - entry.iconInset - Theme.menuIconSize - 10
                        }
                        Text {
                            id: label
                            textFormat: Text.PlainText
                            objectName: "menuLabel"
                            Layout.fillWidth: true
                            text: row.modelData.label
                            color: row.modelData.danger ? Theme.danger : Theme.text
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                            elide: Text.ElideRight
                        }
                        KeyCaps {
                            id: caps
                            shortcut: row.modelData.shortcut || ""
                        }
                        Icon {
                            id: checkMark
                            visible: row.modelData.checked === true
                            name: "check"
                            size: 16
                            color: Theme.text
                            Layout.preferredWidth: 16
                            Layout.preferredHeight: 16
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !entry.off
                        cursorShape: Qt.PointingHandCursor
                        onEntered: root.currentIndex = row.index
                        onExited: if (root.currentIndex === row.index) root.currentIndex = -1
                        onClicked: root.activate(row.index)
                    }
                }
            }
        }
    }
}
