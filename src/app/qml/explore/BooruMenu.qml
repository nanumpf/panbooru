import QtQuick
import QtQuick.Layouts
import Panbooru

// The booru menu of the search field: one row per usable booru (icon and name), a check mark on
// the one the view searches. Nothing else. Up/Down move, Enter or Space picks, Escape closes
// and gives focus back to `opener` (the search field). Appears and closes without animation.
//
//   BooruMenu { boorus: BoorusController.usable; current: view.booru; opener: field
//               onPicked: id => ... }     button.onClicked: menu.toggle(button)
Popover {
    id: root

    property var boorus: []      // [{id, name, icon}]
    property string current
    property int currentIndex: -1
    signal picked(string id)

    objectName: "booruMenu"
    enter: Transition {}
    exit: Transition {}

    onAboutToShow: currentIndex = Math.max(0, boorus.findIndex(b => b.id === current))

    function _step(dir) {
        const n = boorus.length;
        if (n === 0)
            return;
        currentIndex = currentIndex < 0 ? (dir > 0 ? 0 : n - 1) : (currentIndex + dir + n) % n;
    }

    function activate(index) {
        const b = boorus[index];
        if (!b)
            return;
        closeExplicit();
        picked(b.id);
    }

    ColumnLayout {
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
            model: root.boorus
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool isCurrent: modelData.id === root.current
                objectName: "booruRow"
                Layout.fillWidth: true
                implicitWidth: Math.max(190, rowLayout.implicitWidth + 18)
                implicitHeight: Math.max(Theme.menuRowHeight, Theme.touchTarget)
                radius: Theme.radiusMenuItem
                color: root.currentIndex === index ? Theme.popupHover : "transparent"
                Accessible.role: Accessible.MenuItem
                Accessible.name: modelData.name
                Accessible.checkable: true
                Accessible.checked: isCurrent

                RowLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 10
                    spacing: 9
                    Item {
                        implicitWidth: 14
                        implicitHeight: 14
                        Icon {
                            objectName: "booruCheck"
                            visible: row.isCurrent
                            name: "check"
                            size: 14
                            color: Theme.blue
                        }
                    }
                    BooruIcon {
                        icon: row.modelData.icon || ""
                        name: row.modelData.name
                    }
                    Text {
                        objectName: "booruName"
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: row.modelData.name
                        color: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: root.currentIndex = row.index
                    onClicked: root.activate(row.index)
                }
            }
        }
    }
}
